# Piano Roll picker pad order

The first pad-filter test build displayed the four pad rows upside down. The picker now follows the same bottom-to-top layout as the MPC surface. Pad A1 is at the bottom left and A16 is at the top right. Each bank follows the same order.

The pad numbers used for note filtering are unchanged. The render regression checks the visible positions of A1 and A16 alongside the existing pad-selection and overlapping-note checks.

The ARM64 render regression and the stripped application self-test passed. The full suite finished with 397 passed and 7 skipped.

The corrected test build at `98f11c9` was installed and launched from the MPC SD card. SSH verified the running binary hash and a responsive control interface. The previous Piano Roll test package is backed up on the card.
