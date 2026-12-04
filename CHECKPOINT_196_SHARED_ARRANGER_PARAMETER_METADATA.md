# Checkpoint 196: Shared arranger parameter metadata adapter

- Added `shared_arranger_fx_parameters.h` to translate legacy arranger effect IDs to the canonical Pad Mixer effect parameter labels and counts.
- The compressor's legacy storage order is mapped explicitly so KNEE, MAKEUP, ATTACK, and RELEASE match their actual values.
- Arranger encoder navigation and compressor parameter rendering now use the shared adapter.
- Delay/Reverb remain at Amount/Mix until their extra parameter storage and DSP wiring are implemented. This is intentionally not presented as a finished common editor.
- Added a standalone C++17 metadata test.

Validation: standalone metadata test compiled/passed with `-Wall -Wextra -Werror`; 246 Python host tests passed, 13 skipped. ARM64 Docker build and MPC Sample device test not run here.
