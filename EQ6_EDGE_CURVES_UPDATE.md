# EQ 6: selectable edge filter curves

Band 1 and Band 6 now have a fourth parameter, CURVE, after the 18 existing band parameters in the wheel navigation sequence.

- Band 1: BELL, LOW SHELF, HIGH PASS (CUT).
- Band 6: BELL, HIGH SHELF, LOW PASS (CUT).
- Navigate with encoder; hold SHIFT and rotate to change the selected curve.
- Gain controls bell and shelf boost/cut; cut modes ignore gain. Frequency and Q remain adjustable. For shelf filters, Q controls transition slope within a safe range.
- DSP uses normalized RBJ biquad filters; analyzer remains active.
- The displayed EQ response is an approximate visualization, not a mathematically exact response measurement.

Device ARM64 build and physical tests are still required.
