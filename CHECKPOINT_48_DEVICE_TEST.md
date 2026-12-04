# Checkpoint 48 — 16 Levels device test candidate

Changes over Checkpoint 47:
- Patterns pad holds schedule repeating one-bar rhythmic masks; releasing stops future bars.
- K1 selects the chromatic root C–B for scales, chords and progressions.
- K2 switches scale note mapping between major and natural minor.
- 16 Levels UI displays K1 root and K2 scale selection.
- SHIFT + 16 LEVELS or exiting the screen stops a held pattern.

Known limitations:
- Patterns restart from their own trigger time, not a quantized sequence downbeat.
- The four-chord progression presets and chord voicings are still fixed major-oriented templates; K2 minor affects Scales mode.
- No live ARM64 build or physical MPC Sample validation has been performed in this environment.
- Test note generation, repeat playback, recorded note placement, and pad release on the actual device.

Run ./hardware-build-check.sh on the Mac before deployment.
