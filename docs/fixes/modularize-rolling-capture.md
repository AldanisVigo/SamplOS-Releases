# Extract the Rolling Capture controller

Main Sample Record and Rolling Capture already shared a review and assignment
screen, but their pending slices, destination pads, overwrite state and
surface handling were coupled to OpenSamplApp. RollingCaptureController now
owns those workflows. The audio callback still writes to the same
preallocated stereo history, which is also used by pitch detection.

Pad selection, display and WAV assignment now call the same slice lookup.
The live recording regression checks continuous chops, mic cleanup, pad
lights, overwrite confirmation, encoder recording and the Rolling Capture
shortcut through its shared WAV assignment.
