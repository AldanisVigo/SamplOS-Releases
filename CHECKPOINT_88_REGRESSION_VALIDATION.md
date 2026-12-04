# Checkpoint 88 — regression validation

Starting from checkpoint 87, updated five stale source-contract tests to expect the current project format `OPENSAMPL 23` instead of `OPENSAMPL 21`.

Added three source-level tests for wet/dry capture routing, project persistence validation, and the UI mode toggle. These are static assertions, not audio integration tests.

## Validation
- `python3 -m unittest discover -s tests`: 197 tests, 13 skipped, 0 failures (184 passed).
- ARM64 cross-compilation: NOT verified in this environment.
- Hardware microphone monitoring, effect DSP, wet/dry WAV audio: NOT verified.
- This is a source checkpoint, not an approved device build.
