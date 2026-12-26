# Song Mode pad picker and Sample Edit audition level

Song Mode previously required navigating a sequence picker with the wheel and
confirming each insertion or removal. B1 now opens the same four-by-four pad
layout as the sequence selector. Each tap on a lit pad inserts an entry after
the highlighted row. The picker stays open for additional taps, BANK cycles
through the sequence banks, and B1 returns to the list. B2 and ERASE remove the
highlighted row immediately. Song row edits remain undoable.

Chop, Pad Layers, and Wave Edit use preview voices outside the normal pad
playback path. These audition voices now carry the identity of the source pad
and follow its MAIN level along with master volume. Layer gain and strike
velocity still scale the preview where applicable. File browser auditions
keep their independent preview level.

The ARM64 Song Mode and Sample Edit surface regressions passed. They cover the
banked grid, immediate removal and undo, and audio levels in Regions,
Threshold, Manual Chop, Slice Tune, Pad Layers, and Wave Edit. The Chop
workspace and Arranger performance regressions also passed. Physical MPC
verification remains a follow-up.
