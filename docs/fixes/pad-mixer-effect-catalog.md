# Pad Mixer effect catalog parity

The Pad Mixer selection wheel previously stopped at the original 17 effects; newer Arranger Mixer effects were inaccessible there. The new pad IDs preserve the original saved IDs and map to the shared Arranger processors. All eight slots can select the extended effects, edit their parameters, control Mix and bypass, and save settings in existing per-sequence insert records. The new parameter controls use the existing type-specific per-slot parameter storage for these IDs.

Extended effects process summed pad audio on bounded source/track/pad buses, with independent histories and asynchronous preparation of expensive delay and pitch buffers. The typed Arranger and saved beat preview use the same processors. The hardware audio thread allocates no new DSP buffers. The available number of concurrent long-history processors is bounded by memory; the allocator expands its prepared pool on the service thread as needed.

## Verification

The ARM64 bank regression passed for every extended effect selection, shared DSP execution, parameter editing and project round trips on H16. A live pad strike through the Utility insert raised the measured signal by about 12 dB as configured. On-device listening and performance remain to be checked.
