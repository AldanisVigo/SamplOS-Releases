# 243 sequence kit persistence development checkpoint — NOT HARDWARE READY

Added version 28 `.osampl` project writer/reader with per-sequence 128-pad sample assignments, slice ranges, envelopes, EQ, and pitch. Loading validates and decodes all kit sample references before changing live slots. Direct arranger-to-grid pattern selection now calls chooseSequence; reset clears kit snapshots. Existing Chop UI is unchanged.

Not complete: per-sequence insert FX and mixer state, safe audio-thread handoff, compiled ARM64 build, device validation. Legacy source-contract tests require revision for v28; 277 tests run, 13 skipped, 8 failed (7 old-format/source assertions and 1 legacy SHIFT+SEQ behavior assertion). Do not deploy this development build.
