# Checkpoint 205 — Compressor renderer placement fix

Moved the existing shared compressor IN/OUT/GR meter renderer from `OpenSamplApp::browserSelectedAudio()` into `OpenSamplApp::draw()`, alongside the shared transfer-curve renderer. This corrects a misplaced lambda referring to drawing-only `g` and `font`, without changing its visual output or any other application behavior.

Validation: three focused Python tests passed. Full ARM64 hardware build and MPC device test NOT run. Arranger compressor live telemetry and full EQ6 parity remain outstanding; do not represent them as completed.
