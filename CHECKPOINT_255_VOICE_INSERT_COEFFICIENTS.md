# 255 — sequence insert coefficient and filter state isolation

For Arranger voices pinned to an immutable sequence insert kit, voice inserts 2, 4, 5, 6 and 10 now use per-voice filter state and/or coefficient values calculated from that kit at note-on. This avoids consulting the currently selected sequence's pad insert coefficients while a different sequence is playing. The global live-pad insert path is unchanged.

The typed pad-bus and post-voice insert chain (including EQ6 and time FX) still uses shared pad state; complete insert isolation is NOT claimed. No hardware compile was performed in this environment. Run `./hardware-build-check.sh` on the Mac before deploying. 291 Python tests ran with 13 skipped.
