# OpenSampl 234 — Chop regression gate correction

The `test_chop_opens_chop_tab` test previously asserted an exact one-line source string from the old CHOP button handler. That assertion was stale after Manual Chop initialization was added in OpenSampl 233. The test now checks that CHOP enters the correct page/tab and initializes Manual mode with zero slices. No production C++ source was changed in this checkpoint.

Host regression: `python3 -m unittest discover -s tests -q` passed.
ARM64 Docker build and physical MPC Sample verification: not performed here. Run `./hardware-build-check.sh` on the Mac before deployment.
