# Checkpoint 126 — Silent time-FX allocation guard

The typed pad FX callback no longer assigns a fresh delay/reverb instance when a bus is silent and has no existing instance. This prevents a retired effect from repeatedly claiming and clearing the same large buffer on silent callbacks. Active instances still process their tails; non-silent input can claim an available instance.

A source-level regression test guards the allocation check and existing no-stealing behavior. This is **not** a compiled DSP test.

## Validation

- Python unittest suite: see `tests/test_typed_time_fx_pool_guard.py` and test log.
- Full JUCE C++ compilation and ARM64 build: not performed (dependency/toolchain unavailable).
- MPC Sample hardware: not tested.

**Device testing: NOT READY.**
