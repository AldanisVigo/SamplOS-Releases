# OpenSampl 264: Arranger source-kit publication conflict fix

Root cause: `publishTypedDrumKit()` previously returned immediately when the
legacy global `(track,pitch)->pad` mapping was ambiguous across patterns.
Two independent sequences can legitimately use the same pitch with different
pad lanes. That return prevented the typed Arranger from receiving its
source-specific `(pattern,track,pitch)->sample` snapshot and left its previous
snapshot active. The renderer already treats the source snapshot as authoritative.

Change: keep global fallback publication conditional on unambiguous mapping,
but always construct and publish the source-specific mapping independently.
Within a single source pattern, conflicting pad lanes for the same pitch are
still rejected.

Verification: Python source-contract regressions added. ARM64 and hardware
playback are not verified by this checkpoint. Specifically test two sequences
with the same sounding pitch but different pad lanes/samples in Arranger.
