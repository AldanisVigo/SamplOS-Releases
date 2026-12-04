# Grid rectangle selection gesture

- Hold the main encoder push button to anchor a rectangular selection at the focused time and pitch/drum lane.
- While holding encoder push, rotate the encoder to extend or contract the selection horizontally at the current zoom increment.
- While still holding encoder push, hold SHIFT and rotate to extend or contract the selection vertically. Releasing SHIFT returns rotation to horizontal expansion.
- Release encoder push to finish. Notes intersecting the rectangle in the current pattern are selected for editing.
- A translucent white rectangle shows the active selection; the white focused-cell outline remains separate.
- K1 fine nudge remains available after selection, and Mixer K1 behavior is unchanged.

This is source-level implementation. Hardware ability to detect wheel rotation while its push switch is held and the full ARM64 build must be checked on device/Mac.
