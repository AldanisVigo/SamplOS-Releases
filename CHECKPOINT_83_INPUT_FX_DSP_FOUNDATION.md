# Checkpoint 83 — Input FX DSP foundation (partial)

- Adds a four-slot input effect chain processed after input gain and before pan/master.
- DSP types currently implemented: high-pass, compressor, saturation, gate, and off. Per-slot bypass, amount, and wet/dry supported in DSP.
- Default all slots OFF; monitoring and existing dry recording remain unchanged until explicitly configured.
- Unit test `tests/arranger_input_fx_test.cpp` compiled and passed on host.

NOT IMPLEMENTED: hardware UI for selecting effects/parameters, thread-safe control publication, project save/load, de-esser, delay/reverb/limiter, wet recording, full regression suite and ARM64/device verification. Do not deploy as a completed input FX system. This is a development checkpoint only.
