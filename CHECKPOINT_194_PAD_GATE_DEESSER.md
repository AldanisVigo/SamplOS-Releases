# Checkpoint 194 — Shared Gate and DeEsser in Pad Mixer

- Pad insert types 16 and 17 now run shared Gate and DeEsser DSP after voice mixing, using per-pad/per-slot state.
- Existing dry/wet mix applies to both effects.
- Pad effect selection cycles through 18 types and UI clamps now permit types 16 and 17.
- Project loader validates insert types through 17.
- Both effects use the existing Amount/Mix parameter editor. Factory preset selection for these types currently falls back to the INIT preset; dedicated presets remain to be implemented.
- No arranger editor consolidation in this checkpoint. Typed track/pad bus paths require separate follow-up verification for these newly exposed types.
- Validation: 246 Python host tests passed, 13 skipped. ARM64 build and device testing not run here.
