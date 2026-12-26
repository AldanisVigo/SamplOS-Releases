# Show child clips in collapsed Arranger folders

A collapsed Arranger folder drew clips on its first track at full height.
Clips on the hidden tracks were represented by a thin strip, so sections
with only child clips could look empty.

The collapsed row now draws full-height blocks for the hidden tracks.
Overlapping child clips share a block, and empty sections remain visible
between blocks. Editable clips from the first track are drawn on top.
Expand the folder to edit an individual child clip.

The ARM64 Arranger performance regression passed. It renders a folded
folder and checks the middle of its row for overlapping child clips and a
single child clip past the first track. It also checks that genuine gaps
and first-track clips retain their appearance. Physical MPC verification
remains a follow-up.
