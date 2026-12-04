# Checkpoint 260 — Typed arrangement source-scoped drum kits

Typed drum playback now resolves a note using its pattern source + track + pitch, not solely global track + pitch. Control-thread publisher snapshots per-pattern sound kits and copies PCM outside the callback. No callback allocations added to the publication path. Missing per-pattern samples are silent instead of falling back to another sequence’s sounds. Existing legacy kit API remains available when no source snapshot is published.

Limitations: typed effects still need source-specific insert processing; typed sequence mapping currently supports the legacy eight pattern IDs. ARM64 compilation and device testing outstanding.
