# Checkpoint 232 — Chop zoom and encoder navigation

- The Chop waveform now honors slot zoom (previously forced to 1x).
- Encoder rotation always cycles through START, END, SLICES, MARKER without becoming trapped at MARKER.
- Encoder push toggles marker selection; the Chop MARKER value shows NONE when deselected.
- SHIFT+encoder changes Chop zoom when no marker is selected.
- Entering Chop and switching into Manual mode deselects the marker, making zoom immediately available.
- SHIFT+encoder marker adjustment remains available when marker selection is on.
- All other Sample Editor tabs retain their previous navigation behavior.

Validation: Python unittest suite executed; hardware ARM64 build and physical device test not performed here.
