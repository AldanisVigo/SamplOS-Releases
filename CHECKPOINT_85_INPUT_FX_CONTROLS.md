# Checkpoint 85 — Input FX UI controls and atomic publication (development)

- Input channel has a selected FX slot (1–4). SHIFT + wheel chooses slot.
- K3 selects effect type (Off, High Pass, Compressor, Saturation, Gate, De-esser, Delay, Reverb, Limiter); SHIFT + K3 sets effect amount.
- SHIFT + wheel push toggles bypass for selected Input FX slot.
- Display shows selected slot, effect, amount and bypass state.
- Effect settings are published via atomics and copied into audio-thread-owned DSP state once per audio block. No UI writes to DSP-owned state.
- All slots default to Off with 100% wet mix and 50% amount; no sound changes until enabled.

Validation: 194 Python tests run, 181 passed, 13 skipped. ARM64 hardware-build-check attempted but unavailable because Docker Desktop is not installed/running in this environment.

NOT READY FOR HARDWARE: project save/load for Input FX, wet recording, mix control, and ARM64 build validation remain unfinished. The FX implementations are early prototypes. Do not deploy to the MPC Sample.
