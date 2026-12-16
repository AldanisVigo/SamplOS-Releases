# SD boot with sample-heavy VST2 instruments

On MPC Sample firmware 1.4.0.8, the Song-mode test build at `5a4e5e3` passed the package checksum and DSP self-test, then repeatedly rebooted during the application launch. It had reached plugin sample-region loading, before the control socket was ready.

## Diagnosis

The VST2 scan runs during initialization and opens multiple voices for each synth before offering those sounds in the UI. A headless probe on the MPC left stock running and capped the probe process at 768 MiB. With the card’s VST2 folder visible, the process logged loading 562 sample regions, reached the cap, and was killed for running out of memory. Hiding only the Plugin Manager G2 bundle reproduced the same result. Hiding the whole VST2 folder let the same binary reach the intentionally unavailable audio endpoint, confirming it had passed startup plugin initialization.

Startup memory pressure is reproducible with this card’s plugin set. The hardware logs did not show why the device reset, and the tests did not establish which individual bundles or target-device builds are responsible.

## Recovery and verification

Renamed `VST2 Plugins` to `VST2 Plugins.disabled-song-test` on the SD card without moving any files off the card. Restored the original checksum-verified test build and its firmware 1.4 Developer Mode root launcher. The card’s existing nested launcher stayed in place.

The actual SD startup script then launched the Song-mode test build. The MPC kept the same boot ID, reported the expected running binary hash, and answered both the runtime and SamplOS status commands. Resident service memory reported by systemd was about 155 MiB after startup. The MPC still showed SamplOS after a temporary USB network interruption. When the link returned, the same build answered its controls on the same boot after 150 seconds of runtime. The Song-mode listening test is pending.

External VSTs are unavailable while the folder has the disabled name. Use a project with samples or built-in instruments for the first Song-mode test. For later VST testing, add compatible packages back selectively and check startup before restoring the full folder.
