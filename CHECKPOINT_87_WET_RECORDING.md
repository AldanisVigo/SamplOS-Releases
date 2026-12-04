# Checkpoint 87 — input FX wet/dry arranger WAV recording

- Arranger streaming WAV capture now selects dry ADC PCM or pre-pan, post-input-gain and post-insert-FX PCM.
- Input FX is rendered once per frame even with monitoring disabled, allowing wet recording without monitor feedback.
- SHIFT+B3 on the Input mixer channel toggles REC DRY / REC WET; B3 without shift continues to toggle monitoring.
- Mixer footer shows REC DRY or REC WET.
- Project v23 stores the recording mode, and v22 or earlier defaults to dry. Input monitoring remains off on load.
- Dry recording preserves the original 32-bit ADC to 16-bit conversion.
- The short sample capture buffer remains dry; the selection affects only arranger streaming WAV recording.

## Validation
- Python suite: 194 tests executed, 13 skipped, 5 failed. Some tests assert earlier literal format versions; failures have not been resolved. See check87-tests.log.
- ARM64 hardware build: not run (Docker unavailable).
- Physical device and listening test: not run.
- Not approved for installation on the MPC Sample yet.
