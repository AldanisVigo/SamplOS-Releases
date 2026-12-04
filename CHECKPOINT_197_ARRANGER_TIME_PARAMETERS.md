# OpenSampl 197 — Arranger Delay/Reverb parameters

- Arranger Delay and Reverb now expose all five canonical Pad Mixer parameter labels.
- Three normalized extra controls per slot feed the shared time DSP, for 32 tracks, master, and input.
- Input, typed arrangement, and legacy arrangement render paths snapshot controls before DSP processing.
- `.osampl` project version 26 saves/restores 34 x 4 x 3 time-effect parameter values, with finite/range validation before applying project state.
- Old project formats default extra controls to 0.5.
- Tests: 249 host tests passed (13 skipped); dedicated C++ FX smoke test passed under -Werror.
- ARM64 Docker build and device testing not performed here.
- Remaining: fully shared graphical editor, wider shared effect selection and routing verification.
