# Checkpoint 103 — Post-insert bus gate and meters

Fixed a routing bug in the audio-clip path: previously a muted/non-solo clip was discarded before the channel insert chain, preventing the FX state from being fed during mute. Audio clips now reach their assigned insert chains regardless of mute/solo; mute/solo is applied once after the FX chain. Channel meters now read post-FX audible output and decay while silent/muted.

This does not connect pattern/sample voices to their Arranger track buses. ARM64 and hardware testing are pending.
