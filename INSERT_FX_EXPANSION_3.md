# OpenSampl Insert FX Expansion 3

Adds four per-pad inserts to the previous 11-item selection list (including EMPTY):

- **Limiter** (11): linked stereo peak envelope with hard ceiling; Amount changes ceiling from -0.45 to -14 dBFS approximately; Mix is dry/wet. Not lookahead / not true-peak.
- **Auto Pan** (12): equal-power LFO, 0.15–8 Hz; Amount changes rate; Mix controls depth. Mono-summed modulation.
- **Reverb** (13): lightweight stereo multitap feedback ambience; Amount controls decay; Mix controls wet level.
- **Delay** (14): feedback echo with 70–330 ms delay, 20–70% feedback; Amount changes both time and feedback; Mix controls wet level.

Use Pad FX > Inserts. Turn encoder to choose slot; SHIFT+turn chooses effect. Press encoder to edit; SHIFT+turn changes Amount or Mix. Existing insert slots and earlier effects are retained.

**Implementation caveats:** The four new processors run on each pad's mixed voice bus, after legacy per-voice insert processing. Therefore inserting a legacy effect *after* one of these four in the rack does not produce exact left-to-right DSP order. Delay/reverb tails continue after the source voice stops. Effect states are allocated on the UI thread when an effect is selected; no delay/reverb memory is allocated in the audio callback. This is an initial lightweight implementation, not a production-quality true-peak limiter or algorithmic hall reverb.

**Testing:** Build and device tests have not been performed here. Run `./hardware-build-check.sh` on the Mac, then test each effect on hardware and watch for CPU use and tail behavior.
