# Insert FX expansion — device-test build

Adds four DSP insert types to the existing four-slot per-pad insert rack:

- TILT EQ: AMOUNT is a two-band low/high tilt, neutral at 50%. This is **not yet a full parametric EQ**.
- COMPRESSOR: AMOUNT simultaneously lowers the threshold and increases ratio; fixed 8 ms attack and 100 ms release.
- SATURATION: AMOUNT increases soft-clipping drive.
- TRANSIENT: AMOUNT below 50% softens attacks, above 50% emphasizes attacks.

All effects retain the existing MIX control. Existing DRIVE and LOW PASS remain available.

## Device workflow

On Pad FX / mixer, hold SHIFT and use B1 to open Inserts. Rotate encoder to choose slot; SHIFT+rotate to cycle effect type. Press encoder to open parameters; rotate to select AMOUNT or MIX and SHIFT+rotate to change value. B3 bypasses a slot.

## Limitations and validation

This is a first functional DSP pass, not the promised full multi-parameter EQ/compressor/transient processors. It has not been ARM64-compiled or tested on an MPC Sample in this environment. Run `./hardware-build-check.sh` before deploying. Audio CPU headroom, clipping, effect parameter persistence, and device controls require testing. Effects process per voice and the four slots are chained in order.
