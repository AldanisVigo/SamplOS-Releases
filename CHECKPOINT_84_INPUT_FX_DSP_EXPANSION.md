# Checkpoint 84 — Input FX DSP expansion (development-only)

Extended four-slot input FX DSP from Off/HighPass/Compressor/Saturation/Gate to include DeEsser, Delay, Reverb and Limiter. All effects use bounded, fixed-capacity storage and do not allocate inside the sample processing function. Corrected the folder-qualified include path in opensampl_app.h to satisfy repository layout tests.

Validation: standalone DSP C++ test compiled and passed; Python unittest discover: 194 tests, 181 passed, 13 skipped. ZIP archive integrity checked.

NOT READY FOR HARDWARE: No hardware UI parameter control or thread-safe control publication, no input FX project persistence, no wet recording selection/routing, no ARM64 build or device verification. The reverb is a basic single feedback delay prototype, not a production-quality room reverb. This ZIP is a development checkpoint only.
