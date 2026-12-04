# OpenSampl 238 — shared manual chop boundaries

- Moved Chop K1/K3/fader handling out of sequence-selector routing into the regular Sample Edit event path.
- In Manual Chop, K1 adjusts selected slice start, synchronizing the preceding slice end; K3 adjusts selected slice end, synchronizing the next slice start.
- Pressing an assigned pad selects its slice for boundary editing.
- Main waveform draws the same manual slice starting markers as Chop, with the selected boundary highlighted and active audition playhead.
- 277 Python tests passed (13 skipped); hardware build and device verification outstanding.
