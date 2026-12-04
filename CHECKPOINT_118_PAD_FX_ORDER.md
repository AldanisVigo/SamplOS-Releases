# Checkpoint 118 — typed pad FX processing-order regression

Added `tests/arrangement_pad_fx_order_test.cpp` to verify that the typed drum renderer executes the per-voice callback before the persistent pad/track bus callback, preserves source-pad and destination-track identities, routes only to the selected track, and stops tail callbacks on reset.

Compile/run: `g++ -std=c++17 -O2 -Isrc tests/arrangement_pad_fx_order_test.cpp -o /tmp/arrangement_pad_fx_order_test && /tmp/arrangement_pad_fx_order_test`

**Not integrated:** The callback still has no binding to the live legacy pad insert DSP in `opensampl_app.cpp`. This test proves callback ordering only, not live FX parity. Device build and physical testing remain pending.
