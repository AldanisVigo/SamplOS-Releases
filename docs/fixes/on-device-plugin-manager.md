# On-device Plugin Manager

Sampler workflows needed a way to browse community effects and install them without moving the SD card to desktop storage. The Sample Mods feed lists MPC effects alongside instruments and other packages for separate hosts. The manager keeps those categories visible and enables installation for compatible MPC SDK packages.

Settings now opens the 320 × 240 Plugin Manager. The computer runs `python3 tools/plugin_relay.py` while connected to the MPC USB network. It fetches the public catalog and original release ZIPs over HTTPS and sends them only in response to an action on the device screen. The card stays mounted on the MPC. The installer validates paths, sizes, manifests, and Linux ARM64 ELF headers, then stages each bundle before publishing it under `VST2 Plugins`. Existing bundles are preserved. After installation, the service thread publishes new effect instances to KnobFX and mixer inserts. Native instrument discovery continues to run at startup.

The catalog comes from [Sample Mods](https://samplemods.com/) under [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/). Release contents are downloaded from their creators. The manager uses the catalog's published ZIP links or the assets on its referenced GitHub release.

## Verification

- Run `python3 -m unittest discover -s tests -v` for the Python suite, including relay catalog, release filtering, and protocol checks.
- Build `make build/mpc-plugin-install-smoke` and pass absolute paths to one or more MPC Sample release ZIPs. The smoke verifies staged installation and duplicate handling. It passed with [ECHO-16](https://samplemods.com/knob-fx/echo-16-mpc/) and [Dust Shot](https://samplemods.com/knob-fx/dberg-beats-mpc-plugins/) on a temporary card directory.
- The computer relay and device transfer were also exercised over localhost with a saved Sample Mods catalog and ECHO-16 release ZIP. The SDK Stereo Delay host smoke verifies that a newly discovered effect resolves an existing insert assignment without restarting, and that repeated discovery leaves it loaded once.
- Physical MPC USB networking, screen interaction, and DSP performance need an on-device test.
