# 242 Sequence kits — IN PROGRESS / NOT FOR HARDWARE

Implemented a first pass at per-sequence 128-pad assignment snapshots (shared PCM, independent per-pad settings), sequence selection snapshot/restore, sequence copy kit duplication, and manual Chop Send creating an empty new sequence starting at Bank A Pad 1.

NOT COMPLETE: project serialization of all kits, all activePattern direct-switch paths, audio thread transition synchronization, per-pad FX insert state, no-free-sequence feedback, and compilation on target. Do not deploy to MPC Sample. Automated test suite: 277 tests, 13 skipped, 1 existing legacy SHIFT+SEQ expectation failure. The source-level tests do not verify the new feature.
