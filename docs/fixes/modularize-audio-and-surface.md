# Separate the audio callback and surface handling

The main app file mixed hardware input, real-time rendering, drawing and
application lifecycle code. The full audio callback now lives in
`opensampl_audio.cpp`. Surface event dispatch and encoder parameter changes
live in `opensampl_surface.cpp`. OpenSamplApp still owns their state and
provides the same runtime entry points.

Scale transposition and trim conversions are shared with the display and
editor. Surface shortcuts use the same project name presets and browser
checks as the rest of the app. The split retains callback order, surface
routing priority and locking. App-wide source-inspection tests read all
three modules.

Verification covers the ARM64 build, Python suite, application self-test,
six display previews, all 18 native regression binaries, and a save/reopen
smoke test using a generated legacy project and WAV on a disposable
SD-card fixture.
