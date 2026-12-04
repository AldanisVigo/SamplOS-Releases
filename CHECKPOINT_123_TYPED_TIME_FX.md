# Checkpoint 123 — Typed pad-bus time effects

Implemented typed Arranger pad-bus delay (type 14) and reverb (type 13) using the legacy algorithms and controls. Sixteen preallocated 16384-frame stereo time-FX states (~2 MiB) are keyed by destination track, source pad, insert slot and type. Pool exhaustion bypasses the time effect without stealing another tail. FX type changes release and clear the associated state.

Validation: Python suite 184 passed, 13 skipped, 565 subtests passed. Full C++ build and ARM target build NOT completed. The current audio-thread state clearing (~128 KiB per released instance), pool lifecycle/retirement and sustained-tail behavior need further real-time testing and optimization before device testing. No claim of hardware readiness.
