# Checkpoint 190 — Arranger limiter DSP fix

The arranger insert chain previously listed Limiter but had no `Type::Limiter` switch case, leaving it as a no-op. The limiter now uses `opensampl_fx::processShared(Effect::Limiter)` with independent per-slot envelope, amount-derived ceiling (1.0 to 0.7), immediate peak attack, and 50 ms release. Existing dry/wet and bypass behavior is unchanged.

Validation: `g++ -std=c++17 -O2 -I src tests/arranger_input_fx_test.cpp` and test executable passed; Python host test suite executed. Device/ARM64 build not performed.

Still partial: full Pad/Arranger FX catalog, editors, and persistence are not unified.
