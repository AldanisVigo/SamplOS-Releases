# Typed Arrangement – Project Persistence Update

Implemented in this milestone:
- Versioned `saveProject` / `loadProject` API serializes typed tracks, patterns, automation lanes, and playlist clips together.
- Project loading is transactional: malformed or mismatched clip references do not replace the existing arrangement.
- Fixed automation-lane authoring: lanes can target audio, drum, and instrument tracks, matching the mixer's existing `track.gain` automation support for audio tracks.
- Added `tests/arrangement_project_roundtrip.cpp` to cover mixed clip types, audio gain automation, round-trip, and invalid-version rejection.

Still NOT implemented or verified:
- Wiring the arrangement mixer to the production MPC Sample audio callback and transport.
- The typed playlist editor and device control mappings.
- Decoding/loading audio assets and linking existing pad banks into drum kits.
- Runtime automation of drum/instrument parameters (only audio gain has a mixer implementation).
- CLAP plugin hosting, Triad-3 graphical instrument pages, and project integration into the device's existing save workflow.
- ARM64 build and physical MPC Sample testing.

This is a source milestone, not a finished playable device build.
