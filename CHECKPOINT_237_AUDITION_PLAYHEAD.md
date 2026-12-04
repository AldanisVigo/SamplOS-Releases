# Checkpoint 237: manual chop audition playhead

The Chop and main sample waveform cursor now select the currently auditioned pad (`manualAuditionPad`) rather than always reading the original capture source pad. The audio engine already publishes normalized playback position separately for each pad through `padPlayhead`. Assigned slices therefore show their own moving cursor from their start marker to their end marker, and switching pads changes the displayed cursor source. No pad-trigger or chop-boundary behavior was changed.

This is a host-test source candidate. ARM64 build and device playback remain unverified.
