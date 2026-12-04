# Checkpoint 107 — Live typed track insert DSP

The typed Arrangement mixer now invokes the existing `arrangerChannelFx` DSP chains for track IDs 0–31 via the pre-gate processor callback. The callback is installed once during app construction before audio starts. The exclusive typed audio path snapshots insert type, amount, mix and bypass controls from atomics before rendering, matching the legacy engine's control snapshot semantics. Mute/solo remains downstream of the insert chain in the typed mixer.

This reuses the live four-slot track insert implementation; it does not create a separate typed DSP engine. The exclusive typed path still needs verification of master bus parity and post-voice pad FX. No device listening or ARM build has been performed. Host tests are not a substitute for device validation.
