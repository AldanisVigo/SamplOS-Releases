# Explode every drum clip on an Arranger track

In the Arranger, SHIFT+Pad13 opens the Cut tool. B3 previously exploded only
the selected drum clip, leaving the rest of the track as full patterns.

B3 now splits the drum patterns across the current track into one row per
absolute pad, inside the same collapsible folder. Each source sequence keeps
its own notes and kit on those rows. Repeated clips share their split
sequences and retain their individual timing, loops, and gain. The edit
preserves the original sequences and their uses on other tracks. The operation
checks track, sequence, and note capacity before applying the split.

The ARM64 Arranger performance regression passed. It covers SHIFT+Pad13 and
B3, repeated clips, different patterns that share pads, a single-pad pattern,
sequence capacity, erasing one split clip, and saving and reopening the folder.
Physical MPC verification remains a follow-up.
