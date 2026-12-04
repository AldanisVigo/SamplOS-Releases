# Checkpoint 227 — Hardware meter follows mixer selection

- Both physical stereo meter strips (CC83/84) are driven from the app's surface-light pass.
- Pad mixer: selected pad's post-insert/post-pan stereo peaks.
- Arranger mixer: selected track's post-insert audible stereo peaks; channel 32 follows input; channel 33/master follows final stereo output.
- Outside mixer: final stereo output. Invalid/no selection also falls back to master.
- Master output measured in audio callback on both typed and legacy paths, without allocation.
- Five segments per strip: three green, one yellow, one red, with dBFS thresholds at -36, -26, -16, -6 and -1 dBFS.
- Caveat: current mixer UI always has a selected pad/track; clearing selection is not exposed. The master fallback works outside the mixer and for explicit master/invalid selection.
- Host Python tests: 274 run, 13 skipped, no failures. ARM64 compilation and physical LEDs remain unverified.
