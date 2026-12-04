# OpenSampl 230 — Manual chop marker preservation and chop LEDs

- Pad 1 restarts sample audition without resetting the existing slice boundaries.
- New live chop boundaries insert in sorted order, preserving previous edits.
- On first entering Manual mode, an untouched default 16-way grid initializes to two slices; subsequent Pad 1 presses never clear it.
- In Sample Editor Chop view, pads 1 through the current slice count light blue and the remaining pads turn off.
- Automated Python tests: passed. Hardware ARM64 compilation and physical pad LEDs: not verified here.
