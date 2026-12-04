# Track Engine 23 — Tempo-safe playback handoff

- Added a bounded command-queue capacity query and transactional preflight for Tempo+Play and Stop+Tempo command pairs.
- Arrangement owner activation now queues a Stop and the current application BPM.
- Arrangement Play now queues the current application BPM before Play. This fixes the previous hardcoded 120 BPM arrangement playback when the project tempo differs.
- Failed capacity checks leave the command queue untouched; no partial command pair is published.
- Added `tests/arrangement_playback_handoff_test.cpp` covering invalid BPM, command ordering, stop and capacity exhaustion.

## Scope and limitations
This checkpoint does **not** wire MPC pad samples into the typed drum renderer. Typed drum output still requires kit/sample registration. Do not treat this as complete playback parity. The legacy playback path remains the default. Hardware playback verification is still needed.
