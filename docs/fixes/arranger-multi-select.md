# Batch Arranger clip edits

Multi Copy could select audio and pattern clips across tracks, but it only
used the group for copying. Its surface handler consumed the trim, fade, and
mute controls before they could edit the selection.

Multi Select keeps the existing Shift + Pad Bank shortcut, wheel selection,
and B3 copy workflow. K1 and Shift + K1 set proportional fades. K3 and
Shift + K3 trim each selected clip within its available source. Pressing Mute
mutes the whole group when any selected clip is unmuted. Pressing it when all
selected clips are muted unmutes the group.

Each control event publishes the updated playlist once. The existing edit
history records the selected clips together, so a single undo restores the
previous state of the group. The remote Arranger pointer also uses the edit
cursor's timeline while Multi Select is open, matching the visible screen.

The ARM64 Arranger regression exercises the selection shortcut, audio and
pattern edits across tracks, hardware position sync, mixed mute, undo and redo,
and the existing group copy workflow. Physical MPC verification remains open.
