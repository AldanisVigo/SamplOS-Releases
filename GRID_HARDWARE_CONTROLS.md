# Grid editor hardware controls — development integration

On SEQ page:

- Top Left: toggle Drum Grid / Piano Roll
- Top Middle: switch between displayed lanes 1–8 / 9–16
- Top Right: cycle record quantization Off, 1/4, 1/8, 1/16, 1/32, 1/64
- Wheel: move edit cursor in 1/64-note increments (4 ticks)
- SHIFT + Wheel: cycle editing tools (name shown above grid)
- Wheel Push: select a note at the cursor, on the currently selected pad (Drum Grid) or its pitch row (Piano Roll)
- SHIFT + Wheel Push: add a note to the current selection
- Note Repeat: execute selected editing tool
- SHIFT + Note Repeat: clear note selection
- Minus / Plus: nudge selected notes left / right by 1/64

Tools: Copy, Paste, Strum Up, Strum Down, Flip X, Flip Y, Flip XY, Chop 1/64, Chop 1/32, Chop 1/16, Randomize, Length +, Length -, Delete, Select Region.

Note: hardware control mapping is implemented in source but not yet tested on the MPC Sample. Some advanced operations remain limited (region selection is a one-step selection on the selected lane, and strum/randomization parameters are fixed). Full Docker/JUCE compilation is still unverified.

## Fine note nudging (K1)

With a MIDI note selected on Drum Grid or Piano Roll, rotate **K1** to nudge selected notes left/right by one internal 1/64-note tick per CC step, regardless of display zoom. The first K1 message establishes its starting position to avoid a jump. Minus/Plus retain zoom-step nudging. K1 retains volume control on the Mixer page. Note: the engine currently resolves 1/64 notes as its smallest time unit; sub-1/64 microtiming is not supported.
