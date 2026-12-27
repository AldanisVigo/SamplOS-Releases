# Nudge and erase in Arranger Multi Select

Multi Select captured Minus, Plus, and Erase before they could reach the
single-clip controls. The selected clips could be trimmed and copied together
but had to be nudged or erased one at a time.

Minus and Plus now use the existing Arranger nudge step for the entire
selection. A clip at a timeline edge limits movement for the group, preserving
all tracks and relative positions. Erase removes the selected clips as one edit.
Shift + Minus restores the erased clips in one undo, and Shift + Plus redoes the erase.

The ARM64 Arranger regression covers a mixed audio and pattern selection,
nudging in both directions with Time Correct, both timeline edges, empty
selections, and erase with undo and redo. Physical MPC verification remains open.
