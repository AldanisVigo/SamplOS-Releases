# Checkpoint 80: Arranger audio playback (device test build)

Adds a disk-backed, bounded four-second stereo PCM WAV cache loaded by a worker thread. The legacy Arranger audio callback mixes cached audio at the clip's timeline position and honors clip gain/fades. No disk I/O or allocations in the per-frame callback. Cache refills for timeline movement and seeking.

Current scope/limitations: playback is for one active stereo 16-bit PCM WAV audio clip at a time (first matching active clip). The reader expects the standard 44-byte WAV layout produced by OpenSampl recording, at the device audio rate. No time-stretch; changing tempo changes playback speed. Track mute/solo and independent track volume are not yet implemented for this legacy audio path. Playback may be silent briefly when seeking until the worker fills the cache. The typed arrangement engine uses a separate output path and is not covered by this implementation.

Validation: 194 Python host tests run, 13 skipped; hardware/ARM64 compile and audible playback not verified. Run ./hardware-build-check.sh on your Mac and test on device.
