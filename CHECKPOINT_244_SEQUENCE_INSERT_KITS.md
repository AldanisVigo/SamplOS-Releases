# OpenSampl 244 — sequence-specific pad insert FX (development checkpoint)

Added sequence-local 128-pad x 4-insert snapshots, including enabled, type, preset, amount, wet/dry, six auxiliary parameters, and all 20 EQ6 parameters. Capture/restore on sequence switches, duplicate on Sequence Copy, empty on new chop sequence, and serialize/deserialize in `.osampl` v29 with strict validation before live project mutation. Legacy v7–v28 project loading remains supported. Existing CHOP editor unchanged.

Validation: 277 Python source/host tests executed; 13 skipped, 8 failed (same pre-existing source contract expectations from v243). No ARM64 compile or hardware run. Audio-thread transition safety and device testing remain outstanding; do not install on device yet.
