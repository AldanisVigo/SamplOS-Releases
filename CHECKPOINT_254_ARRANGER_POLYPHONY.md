# Checkpoint 254: Arranger overlapping-pad voice isolation

- Arranger-triggered notes now allocate from the 128-voice polyphonic pool even when they have no explicit note length. Previously these notes reused `voices[pad]`, so two simultaneous clips playing the same pad index could overwrite one another.
- Keeps live pad audition behavior unchanged.
- This is a targeted correctness fix, not a claim of complete insert FX isolation. Post-voice EQ6/time FX and several coefficient caches still depend on active pad state.
- Requires a fresh ARM64 build on Mac. Do not deploy this source as a final release until remaining routing is addressed.
