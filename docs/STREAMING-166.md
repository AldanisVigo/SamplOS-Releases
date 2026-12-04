# Checkpoint 166: streaming voice cursor

Adds `StreamVoiceCursor`, a real-time-safe read adapter combining the immutable
attack preload with the background WAV reader. It supports sequential frame
reads, block leases, misses/underrun counting, and release at buffer boundaries.

**Integration status:** This component is NOT connected to OpenSamplApp's
legacy polyphonic renderer. That renderer still accesses `Sample::stereo`.
The next step must address shared per-sample worker contention between
independently positioned voices, lifetime and file-loading policies before
replacing RAM-backed sample reads. Do not deploy as live disk streaming.
