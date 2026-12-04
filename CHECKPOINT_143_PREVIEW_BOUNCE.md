# Checkpoint 143 — project preview offline WAV bounce (source checkpoint)

Save, Save As and Overwrite now invoke `renderProjectPreview` after the `.osampl` file has been committed. It stops playback, creates a separate offline arrangement mixer, decodes referenced audio, builds the drum kit, applies the arranger channel and master FX chains, streams a stereo 16-bit PCM WAV to a sibling temporary file and atomically replaces the sibling `.wav`. Preview failure is tracked separately from project write success. Rendering is bounded to 10 minutes and includes 2 seconds of tail.

## Validation
- Python: 230 tests, 217 passed, 13 skipped.
- Host C++: `test_project_preview_capture.cpp` compiled and ran.
- Full MPC ARM64 application build: NOT VERIFIED in this environment (Docker/target toolchain unavailable).
- Hardware playback: NOT VERIFIED.
- Caveat: typed drum pad insert FX are not reproduced in this offline bounce; channel and master FX are included. Do not treat as full FX parity yet.

Run `./hardware-build-check.sh` before device deployment. Do not install this source checkpoint as a tested MPC binary.
