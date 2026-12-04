# Checkpoint 104 — Legacy pattern voices into Arranger track inserts

The legacy pattern scheduler now passes its clip track to each triggered voice. Voice state carries track identity, so the same pad can play on different Arranger tracks without cross-routing. Sequenced voices accumulate into the fixed-size track bus (with track gain/pan) and are processed alongside audio clips by the per-track four-slot insert chain before mute/solo and Master. Direct pad audition and ordinary sequencer voices retain the original pad bus.

**Limitation:** Arranger-routed voices currently bypass the *post-voice pad insert* stages (types 11–15); voice-level pad inserts (types 1–10) still run. The typed arrangement engine's exclusive audio callback remains a separate path. No ARM64 build or device test has been performed.
