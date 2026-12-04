# OpenSampl 214 — shared editor parity

- Pad and Arranger already invoke the **same** EQ6 and Compressor rendering lambdas and the same editor-frame renderer. No duplicate EQ6 graphics have been introduced.
- Fixed the actual Arranger EQ6 visual discrepancy: Arranger EQ6's zero-initialized 20 atomic parameters collapsed all six band frequencies to 30 Hz and set gains to -18 dB. Fresh Arranger EQ6 slots now use the same 80/220/600/1700/4700/12000 Hz, 0 dB, Q=0.4-normalized, bell defaults as Pad EQ6.
- For loading project versions before v27, Arranger EQ6 now receives the same neutral defaults instead of twenty 0.5 values.
- Existing v27 project EQ6 parameters are preserved; loading one with previously saved bad zero values does not silently override user edits. Resetting that EQ6 to flat or starting a fresh project may be necessary.
- Both mixers still have different outer navigation/header/footer conventions. This change fixes the demonstrated EQ6 rendering/data mismatch; it does not claim full outer-shell pixel parity.
- Added regression checks for shared renderer calls and neutral defaults.
