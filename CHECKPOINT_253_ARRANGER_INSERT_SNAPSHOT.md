# Checkpoint 253: Arranger insert snapshots (partial)

- Published immutable per-sequence insert kits alongside sound kits.
- Arranger voices hold a lifetime-safe snapshot of their originating sequence's insert assignments.
- Voice insert selection and amount/mix for types 1-10 now follow the originating sequence, not the active UI pad.
- Voice pitch modulation rate/depth and stretch use originating sequence sound data.
- Outstanding: per-sequence coefficient caching for several voice inserts; per-sequence post-voice bus inserts (types 11-17), including EQ6 and time FX; ARM64 compilation and hardware tests.
- Do not deploy this checkpoint until those are addressed.
