# Extract AI sample generation into GenerateController

`src/opensampl/opensampl_generate.cpp` still implemented the generation workflow as `OpenSamplApp` members, with its stage enum, prompt editor, context, progress, cancellation and worker future stored in `opensampl_app.h`. Other subsystems reached into those raw fields to decide whether generation was open or busy.

## Change

- Added `src/opensampl/opensampl_generate.h` defining `GenerateController`, with a private `Impl` owning the generation stage, prompt editor, context, confirmation state, consumed pads, original sample, worker future and atomics.
- Reworked `opensampl_generate.cpp` into the controller implementation: `surface`, `open`, `draw`, `service` and `shutdown`, plus read-only `closed`, `active`, `promptOpen`, `confirmOpen` and `busy` accessors.
- Moved the generation context and progression genre helper into the controller.
- Removed the generation fields and method declarations from `OpenSamplApp`; the app now owns a `GenerateController` initialized next to the SmartKit and mixer preset controllers and delegates the settings action, surface routing, prompt lights, drawing, servicing and destructor shutdown to it.
- Replaced cross-file raw-state checks in arranger routing, device dialogs, display scheduling, edit history, remote pointer routing and timing with controller accessors.
- Added the generated harmony-header dependency for `opensampl_generate.o` to `Makefile`.

The prompt, confirmation, process spawning, progress parsing, SD output, pad replacement check and UI layout are unchanged.

## Verification

- ARM64 Docker build: `make -j4` succeeds with `-Wall -Wextra -Werror`.
- Python suite: `Ran 404 tests ... OK (skipped=23)`.
- Native regressions pass: arranger audio/automation/performance edits, chop workspace navigation, expansion index, external MIDI recording, levels/ratchet recording, live multi-pad chopping (`Live multi-pad chopping passed with per-pad slices, lights and WAV assignment`), MIDI sync output, pad mixer banks, pad onset/lights, piano pad view, quantize triplets, sample browser index, sample edit controls, sequence arranger monitor and song/sequence handoff.
- `native-session-smoke` was not run because it requires a disposable SD-card copy containing the sample projects.
