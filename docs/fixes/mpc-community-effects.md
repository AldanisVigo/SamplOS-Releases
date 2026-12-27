# MPC Sample community effects

The external VST host already loaded MPC SDK binaries, but KnobFX selection wrapped around the built-in effects. The insert editor relied on the SamplOS editor API or a SamplOS panel skin, so standard SDK effects exposed only host mix and bypass.

The effect selector now uses the full external catalog. A compatible plugin can run at its default settings as a Master KnobFX assignment, with the existing wet/dry control and take automation. The generic mixer editor uses the SDK’s [Knob FX manifest mappings](https://github.com/inmusic-software/mpc-plugin-builder-sdk/blob/main/docs/knob-fx.md). It reads the normalized program defaults at discovery and applies edits on the render thread. The parameter overlays travel with the existing insert controls for project saves, reorder, copy/paste and channel presets. Master DSP instances are prepared on demand with the other racks, reducing the number of copies initialized during startup.

## Verification

Run `make build/mpc-effect-smoke` and pass the absolute path to a test card directory with the SDK's Stereo Delay bundle under `VST2 Plugins`. Use the original `MxSd` build with program 0 unchanged. In its installed `plugin.json`, use the following mapping for the fixture.

```json
{
  "knobs": [{"parameter": 2, "label": "Time"}, {"parameter": 7, "label": "Mix"}, {}],
  "shiftKnobs": [{"parameter": 7, "label": "Mix"}, {"parameter": 0, "label": "Sync"}]
}
```

The host smoke passed against the SDK example built as a native Apple Silicon library. It checks catalog selection, both knob banks, duplicate mappings, independent insert instances, track/pad/master DSP, rack recreation, and the KnobFX wet/dry control. The Python suite passed on macOS with 381 passing and 23 platform-dependent skips. The Linux Docker build and on-device ELF loading still need verification.
