# Checkpoint 201 — Arranger FX editor compiler fix

Removed unused selectedValue local in OpenSamplApp::draw() (reported by ARM64 -Werror build). No DSP or control behavior changed. Python host test suite passed. Full ARM64 build must be rerun on device-build host.
