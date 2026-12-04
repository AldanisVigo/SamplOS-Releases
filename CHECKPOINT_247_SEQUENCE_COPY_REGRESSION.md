# Checkpoint 247
- Corrected seven legacy test modules to expect current OPENSAMPL 29 format, and sequence selector test to expect immediate SHIFT+SEQ with `chooseSequence(target)`.
- Fixed destination sound-kit reset in `duplicateSequence` when the source has no snapshot, preventing stale destination pad sounds surviving a replacement.
- Added three source-level regression checks for sequence copy confirmation and clean chop destination.
- 285 automated tests run, 13 skipped, zero failures (source-level tests do not substitute for ARM64 compile/hardware validation).
- ARM64 build still blocked by unavailable JUCE dependency in this environment. Not device-ready.
