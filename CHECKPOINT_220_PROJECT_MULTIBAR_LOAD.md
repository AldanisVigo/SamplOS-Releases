# Checkpoint 220 — Multi-bar MIDI project load fix

The user-provided `BapTest.osampl` has 201 MIDI notes and six playlist clips. Its note starts reach 993 (in sixteenth-of-microtick grid units), but the version-219 loader rejected any `n.start >= 256`. Thus the loader returned false before restoring any MIDI/playlist state. The project file itself contains the data.

The loader now accepts note starts and lengths up to 16 bars (`16 * 256` MIDI grid units). The project is not rewritten. Regression tests include all 201 MIDI rows from the supplied file without private sample paths.

This fixes the demonstrated validation failure. Full device integration, JUCE build, and hardware save/reload still require verification.
