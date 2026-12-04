# Checkpoint 125 — Typed time-FX retirement

- Added per-instance consecutive-silence tracking to the fixed 16-instance time-FX pool.
- After two seconds of quiet input, wet output, and filter state, releases an instance into the existing incremental buffer-clear lifecycle.
- Clears the counter on instance assignment and release; active signals reset the silence counter.
- Does not allocate in the audio callback.

## Validation
- `python3 -m unittest discover -s tests -q`: 197 run, 184 passed, 13 skipped.
- `./build.sh`: blocked before compilation because JUCE 9.0.5 cannot be cloned (github.com DNS unavailable).
- C++ compilation, ARM64 target build, device tests: **not performed**.

## Device readiness
NOT READY. Stage pinned JUCE 9.0.5 and the ARM64 toolchain, build, run targeted audio tests and check CPU/memory usage before device testing.
