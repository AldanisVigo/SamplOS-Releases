# Checkpoint 181: Shared drive DSP (partial FX consolidation)

Both the Pad Mixer DRIVE insert and the Arranger Mixer SAT insert now call
`opensampl_fx::processDrive()` in `shared_fx_drive.h`. This removes their
independent saturation implementations. Their slot controls, processing chains,
and effect editors are **still separate**. This is not full FX unification.

The kernel is stateless and allocation-free; it applies normalized tanh drive
with amount clamped to [0,1]. Existing wet/dry and bypass remain in the caller.

Device compilation and on-device behavior are not verified by this checkpoint.
