# Extract browser search into BrowserSearchController

The sample and keygroup text-search screen (`opensampl_browser_search.cpp`) was implemented as `OpenSamplApp` members. Its keypad editor, background scan worker, cancellation flag, result list, query/error strings and row selection lived in `opensampl_app.h`, and unrelated screens read those fields directly.

## Change

- Added `src/opensampl/opensampl_browser_search.h` defining `BrowserSearchController`, its result item/vector types and a private `Impl` owning the search screen state and worker.
- Reworked `opensampl_browser_search.cpp` into the controller implementation: open/close, surface routing, editing keypad handling, background search service, auditioning and drawing. `searchBrowserSamples` remains an `OpenSamplApp` static entry point so existing callers and native tests keep working.
- Kept `drawBrowserKeypad` as a shared `OpenSamplApp` drawing helper used by both browser search and expansion search.
- Replaced the raw fields and methods in `OpenSamplApp` with a `BrowserSearchController` member and accessors (`active`, `editing`, `busy`, `results`, `query`, `requestRefresh`, `close`, `surface`, `draw`, `service`, `shutdown`).
- Updated app routing/drawing/lights/service, expansion browser refresh/ownership checks, device-activity detection and sample match to use the controller accessors.

Search indexing, query matching, keypad behavior, result preview, load/insert flow and overlay rendering are unchanged.

## Verification

- ARM64 Docker build: `make -j4` succeeds with `-Wall -Wextra -Werror`.
- Python suite: `Ran 404 tests ... OK (skipped=23)`.
- Native regressions pass: arranger audio/automation/performance edits, chop workspace navigation, expansion index, external MIDI recording, levels/ratchet recording, live multi-pad chopping (`Live multi-pad chopping passed with per-pad slices, lights and WAV assignment`), MIDI sync output, pad mixer banks, pad onset/lights, piano pad view, quantize triplets, sample browser index, sample edit controls, sequence arranger monitor and song/sequence handoff.
- `native-session-smoke` was not run because it requires a disposable SD-card copy containing the sample projects.
