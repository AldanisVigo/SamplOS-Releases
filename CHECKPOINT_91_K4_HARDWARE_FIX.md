# Checkpoint 91 — MPC Sample encoder fix

Replaces unsupported `SurfaceControl::K4` with **SHIFT + K2** for the selected Input FX slot wet/dry mix. Normal K2 continues to control input pan. The rest of Checkpoint 90 is unchanged.

Run `./hardware-build-check.sh` on your Mac. Full ARM64 build and physical hardware behavior have not been verified in this environment.
