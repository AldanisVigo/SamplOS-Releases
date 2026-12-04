# OpenSampl 158 — Block-rate control snapshots

Changes in `src/opensampl/opensampl_app.cpp`:
- Snapshot input capture gain/wet mode, input monitor state/pan, master gain and volume once per audio callback rather than for every frame.
- Snapshot playlist-mode and aggregate track-solo state once per callback; avoid scanning all solo controls for every frame.
- No changes to sample interpolation, DSP formulas, effects, voice allocation or polyphony.

Control changes can take effect at the next audio buffer rather than the next sample (maximum one callback of latency). This is intentional and consistent with other block-rate snapshots.

Validation: `python3 -m unittest discover -s tests`: 240 tests, 13 skipped, zero failures. Full ARM64 build and hardware performance not verified. Compare `os-audio-perf` before/after under the same workload.
