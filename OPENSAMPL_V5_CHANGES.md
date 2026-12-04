# OpenSampl development pass — project v5

## Implemented in source
- Per-pad reverse playback, using the selected sample start/end region.
- Per-pad forward/reverse looping of the selected region.
- New control commands `os-reverse <pad 1..16> on|off` and `os-loop <pad 1..16> on|off`.
- Mixer display shows reverse/loop state for the selected pad.
- Project format v5 persists both switches; v1–v4 project loading remains supported with both switches off.

## Validation
- Five source-level Python regression checks passed.
- C++ build and MPC hardware verification **not performed** in this pass. Source checks are not compilation or DSP tests.
- Existing control assignments remain provisional, not verified SampQOL parity.

## Known limitations
- Loop boundary has no crossfade, so discontinuities can click.
- Reverse direction changes take effect at the next voice trigger.
- The current audio engine uses one active voice per pad, not full polyphony.
- SampQOL menu and control parity is not established.
