# Checkpoint 115 — Pad bus reactivation buffer correctness

Fixed a stale-frame bug in the typed drum pad/track bus renderer: when a previously retired bus was reactivated, its old accumulated sample could be added to the first new sample because only currently active buses were cleared at the start of a frame. The bus accumulator is now zeroed at activation before adding voice audio.

Added a focused C++ regression test for retirement and retrigger that compares the first active sample on each trigger.

Validation: `g++ -std=c++17 -O2 -Isrc tests/arrangement_pad_kit_test.cpp -o /tmp/opensampl115_pad_test && /tmp/opensampl115_pad_test` passed.

Not yet done: wiring the typed pad buses into live legacy pad FX, full regression suite, ARM build, MPC Sample device testing.
