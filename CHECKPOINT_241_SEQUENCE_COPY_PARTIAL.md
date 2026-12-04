# Sequence selector/copy implementation (partial)
- SHIFT+SEQ opens selector immediately.
- Selector visual pad orientation: 1 bottom-left, 16 top-right.
- SHIFT+ERASE in selector starts source selection; lit source required.
- Destination unlit copies step grid, MIDI notes (fresh IDs), and bar length; occupied destination requires B1 confirmation, B3 cancellation.
- Copy switches to destination.
- LIMITATION: sample pad assignments and mixer parameters remain global, not sequence-specific; this is NOT full sequence sound-copy parity.
- VALIDATION: Python suite 277 tests, 13 skipped, one failure: existing test expects old one-second SHIFT+SEQ hold behavior. ARM64 compile and hardware not run.
