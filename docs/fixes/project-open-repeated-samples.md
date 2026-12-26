# Reuse decoded samples when opening a project

Opening a project with many sequences that reused the same kit could exhaust
the MPC Sample's RAM. The loader decoded each pad reference into a separate
stereo buffer. The reported project referenced 19 audio files 1,329 times,
and its load was killed inside a RAM-limited ARM64 container.

Project loading now shares one decoded buffer per resolved sample path
across sequence kits, pad layers, legacy pad rows, and the Flexer scratch
source. Each pad and layer retains its own edits. Each load reads the files
afresh, so reopening a project picks up changes on the card.

The same project opened after the fix in the 1,500 MiB ARM64 container.
It loaded 158 clips with 346 MiB peak process memory. All 1,313 sequence pad
references shared 19 buffers. The Arranger regression passed and confirmed
that reopened kits and layers share a buffer while retaining their
individual gain and trim settings.
