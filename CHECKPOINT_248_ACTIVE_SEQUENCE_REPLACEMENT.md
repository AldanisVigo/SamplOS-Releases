# Checkpoint 248 — Active destination replacement

Fixed duplicateSequence when destination equals activePattern. Previously chooseSequence(destination) skipped restoreSoundKit because it was already active, leaving the replaced sequence's old sounds audible. Now requests voice retirement, releases held pads, restores cloned sound/insert kits, and resets editing position. Other sequence copy behavior and CHOP workflow unchanged.

Validation: Python source/regression suite; no ARM64 compilation or MPC Sample device validation.
