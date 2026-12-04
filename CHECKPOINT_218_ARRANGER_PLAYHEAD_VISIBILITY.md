# OpenSampl 218 — Arranger playhead visibility

The Arranger playhead was gated behind `playlistMode`, which could hide the
indicator even while the transport was playing. The timeline now renders the
playhead whenever the transport is running and shows the editing-cursor
position while stopped. The BAR readout follows the running transport as well.

Follow Playhead still determines whether the camera follows the running
playhead; disabling follow leaves the viewport stationary and allows the
playhead to move off-screen. The loop overlay and clip rendering are unchanged.

This change has not been compiled or visually tested on MPC Sample hardware.
