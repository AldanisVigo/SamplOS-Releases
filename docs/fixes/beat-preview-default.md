# Project browser automatic previews

Opening Projects to save a beat could immediately play the currently highlighted beat. Automatic project preview was enabled when the application started, and entering Projects, scrolling through saved beats and completing a save all use that setting.

Automatic project preview now starts off. K1 still enables automatic audition, and tapping any pad plays the highlighted project's preview on demand. Saving a project continues to render its preview WAV for later audition.

## Verification

The project manager and preview regression suites passed all ten checks, including the disabled default, manual audition, K1 control and preview WAV generation after a save.

To check on the MPC, start SamplOS, open Projects from Main with B2 and scroll through the saved beats. Confirm the screen shows automatic preview off and that scrolling stays silent. Tap a pad to hear the highlighted beat, then turn K1 to enable automatic audition if desired.
