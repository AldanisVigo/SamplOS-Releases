# Track Engine 28 — legacy three-band pad EQ parity (partial)

- Captures low/mid/high pad EQ values in immutable drum-kit snapshots.
- Applies the same three-band one-pole split and dB gain calculation as the legacy sampler, per voice.
- Resets EQ history on every note trigger, including voice stealing.
- Does not yet implement four insert FX slots, master FX, or modulation; typed engine remains opt-in.
- Hardware/ARM64 build unverified.
