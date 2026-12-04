# OpenSampl insert effects expansion 2

Adds four per-pad insert types to the existing four-slot rack:

- BITCRUSH (type 7): bit depth reduction (16 to 4 bits) and sample-and-hold downsampling. Amount controls both; Mix blends wet/dry.
- STEREO WIDTH (type 8): mid/side width (0% mono, 50% original, 100% expanded). Mix blends wet/dry.
- TREMOLO (type 9): per-voice amplitude modulation; Amount increases both depth and rate (1–14 Hz). Mix blends wet/dry.
- HIGH PASS (type 10): one-pole high-pass filter with logarithmic cutoff (30–7500 Hz). Mix blends wet/dry.

Existing effects (0–6), rack controls, and project storage are unchanged. New effects use the existing Amount and Mix parameters. Type cycling now wraps at 11 entries.

## Validation
Source inspected for type indexing, state reset and effect dispatch. Full ARM64 compilation and physical MPC Sample testing have not been performed here.

## Device testing
1. Build with `./hardware-build-check.sh`.
2. Open Pad FX mixer -> Inserts. SHIFT+encoder cycles through new effect types.
3. Try each on a stereo drum loop and compare bypassed vs active, including Mix=0% and Mix=100%.
4. Confirm saving/loading project retains effect type and parameters.
