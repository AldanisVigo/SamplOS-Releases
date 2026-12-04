# Checkpoint 186 — shared time-based DSP

Pad Mixer Delay and Reverb now call `opensampl_fx::processTimeFx` in `src/opensampl/shared_fx_time.h`, preserving the original Pad Mixer algorithm and per-pad state. Arranger Mixer Delay and Reverb also call that function, using separate per-track state and initial defaults for the three Pad Mixer extra controls. The arranger parameter editor is NOT yet unified, and its previous time-FX behavior changes as a result of adopting the canonical algorithm. Other FX chains remain separate. Host unit tests were run; ARM64 and hardware tests not performed.
