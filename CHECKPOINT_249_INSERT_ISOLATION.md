# Checkpoint 249 — Missing insert snapshot isolation

- `restoreSoundKit` now restores default-disabled insert parameters when the requested sequence has no insert snapshot, preventing previous sequence FX from bleeding through.
- `chooseSequence` initializes a missing insert kit independently of whether the sound kit exists.
- `duplicateSequence` copies an empty insert kit when the source has no insert snapshot rather than leaving the destination without a snapshot.
- Added 3 source regression tests (`tests/test_sequence_insert_isolation_249.py`).

Validation: `python3 -m unittest discover -s tests -q` — 289 tests, 13 skipped, 0 failures. No ARM64 compilation or physical MPC Sample testing in this environment. The current suite is largely source-contract tests; device readiness still requires successful ARM64 build and playback validation.
