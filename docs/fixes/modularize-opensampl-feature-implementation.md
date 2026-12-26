# Split the remaining OpenSampl implementation by feature

OpenSamplApp mixed initialization, device event routing, drawing, project
coordination, sample streaming, voice DSP and edit logic in its main
implementation. The main source now contains 490 lines. Dedicated modules
handle the display, editors, sequencer, browser, instruments, mixer,
automation, recording, voice playback, project dialogs and background work.

PagePainter shares graphics primitives and insert widgets among the page
views. Surface handlers consume events in their original priority order.
The audio callback keeps a fixed set of per-block snapshots, dispatches
typed and legacy playback exclusively, and invokes separate frame stages
for Levels, sequencing, voices, pads, clips and track mixing. The stage
interfaces borrow callback state without allocating. The application still
owns the real-time state and thread lifetimes, with feature state and voice
models declared in their own headers.

The ARM64 Docker build, Python suite, 18 native regression binaries, six
display previews, audio self-test and project save/reopen smoke test use the
same entry points. The project smoke test uses a disposable synthetic SD
fixture. Physical MPC verification is separate.
