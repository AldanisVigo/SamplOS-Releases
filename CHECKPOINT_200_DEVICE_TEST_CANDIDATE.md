# OpenSampl 200: device-test candidate (not hardware-validated)

The arranger FX UI now synchronizes bypass state when K3 changes the effect type on input, track and master insert pages. EMPTY is bypassed; choosing an effect activates it. Input FX status labels use the shared catalog. Existing four-slot chains, typed track buses, compressor, delay/reverb and Gate/DeEsser code are retained.

## Build on Mac

```sh
./hardware-build-check.sh
```

Do not install if this build fails. This environment cannot run the Docker ARM64 build or validate the MPC Sample hardware.

## Hardware smoke test (after successful ARM64 build)

1. Open Arranger Mixer and select a track, then Shift+B1 to open its inserts.
2. Use the wheel to select each of four slots, Shift+Wheel to change effect type. Select EMPTY and verify OFF; select Gate or DeEsser and verify ON.
3. Turn K3 to choose another effect; confirm its ON/OFF status follows the type, including EMPTY.
4. Push Wheel to enter detail; wheel selects parameters; Shift+Wheel edits them. Confirm changes are visible.
5. Repeat for INPUT and MASTER channels. Confirm effects remain independent by switching channels.
6. Play audio through a track with Gate, DeEsser, Compressor, Delay or Reverb and listen for processing; verify bypass. Repeat on input and master.
7. Save `.osampl`, reopen, and verify effect types, bypass, amounts, mixes and Delay/Reverb extended parameters.
8. Stop/restart and verify headphone insertion still mutes built-in speaker.

These steps are *test instructions*, not claims that they passed. The current arranger catalog still has nine effect choices; the pad catalog has eighteen. Complete one-engine parity and shared editor extraction remain future work.
