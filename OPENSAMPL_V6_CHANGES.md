# OpenSampl development pass v6 — 4 pad banks

Implemented in source:
- Four banks (A–D) with 16 pad slots each (64 independent slots/voices).
- Physical pad events route to the selected bank. Note-off uses the bank captured on note-on.
- Wheel changes bank on Pads page (provisional mapping, not verified SampQOL parity).
- `os-bank A`, `os-bank B`, `os-bank C`, `os-bank D` select bank remotely.
- Per-bank sample assignments, trim, pitch, reverse, loop, gain, pan and mute.
- Eight sequencer patterns now have 64 lanes each. All banks can sound in a pattern.
- Chopping targets the 16 pads within the source bank.
- Project format 6 persists 64 slots, 64 sequencer lanes and selected bank. Loading project versions 1–5 remains supported.
- Default autoload now supports `pad01.wav` through `pad64.wav`.

Validation:
- 9 focused Python source integration checks passed in this environment.
- Full host suite: 76 tests, 1 outdated v5 assertion fixed for v6; 8 errors remain due to missing systemd development headers/libraries in this environment. Re-run on the Mac.
- C++ application not compiled in this environment. No MPC hardware testing performed.

Known gaps: bank wheel mapping provisional; project load is not fully transactional when a sample fails to load; runtime audio concurrency and memory usage require hardware testing; SampQOL parity remains unverified. This is a development source snapshot, not a finished OS.
