# Checkpoint 257: sequence-owned Arranger EQ6

- Computes EQ6 RBJ biquad coefficients from each immutable sequence insert snapshot at voice start.
- Processes six EQ6 bands with per-voice filter memory before the Arranger track bus.
- Retains live pad EQ6 processing unchanged.
- Delay and reverb are still shared/live-pad bus effects and require separate sequence tail routing.
- ARM64 build and MPC hardware validation pending.
