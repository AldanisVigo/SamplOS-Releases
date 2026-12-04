# OpenSampl 269 — Pad playback settings

Based on 268 (which built upon the working 267 Arranger fix).

- Sample Edit navigation: TRIM, CHOP, PAD, TUNE, ENV, EQ, MOD, STRETCH, LOOP.
- PAD page: ONE SHOT (Gate off) / PAD HOLD (Gate on), per pad.
- The existing per-pad `gated` property is used by the voice engine and saved/restored with sound kits and projects.
- Updated legacy navigation tests for nine tabs and added a PAD playback-mode contract test.
- Python test suite: 303 tests, 13 skipped, zero failures.

## Device validation required

Run `./hardware-build-check.sh` on macOS with Docker Desktop running. This environment did not have Docker available, so ARM64 compilation and hardware behavior remain unverified.

After a successful build, verify PAD is between CHOP and TUNE, SHIFT+encoder changes ONE SHOT/PAD HOLD, and releasing the pad stops PAD HOLD while ONE SHOT continues. Save/reload and switch sequences to check persistence. Confirm Arranger drum/chop playback remains correct.
