# Insert FX visual redesign (hardware preview)

- Distinct accent palettes for each of the 15 insert types.
- Three large rotary dials per parameter bank, with value arcs and selected-parameter outlines.
- Automatically paged parameter banks (encoder scrolls through all existing parameters).
- Live input activity trace and peak-level bar driven by existing pad audio meters.
- Existing insert DSP, parameter mappings, navigation and bypass are unchanged.

The animated trace shows input activity, **not** gain reduction, EQ response, or an FFT. These more detailed effect-specific visualizations need dedicated DSP metering and are not part of this initial visual update.

Build on the supported ARM64 Docker environment with `./hardware-build-check.sh` before deploying. Hardware display and frame-rate behavior are unverified.
