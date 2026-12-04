# OpenSampl 251 — sequence voice EQ isolation (partial)

Fixed a legacy arranger voice EQ collision: different sequence voices playing the same pad index now retain their own low/mid/high EQ gains, computed when the voice starts. Previously the shared pad EQ cache was overwritten by whichever voice rendered last.

Validation: python3 -m unittest discover -s tests -q — 291 tests, 13 skipped, 0 failed.

Remaining: sequence-scoped insert FX routing (legacy and typed arranger), full ARM64 build, hardware playback verification. This is NOT a device-ready build. No CHOP editor changes.
