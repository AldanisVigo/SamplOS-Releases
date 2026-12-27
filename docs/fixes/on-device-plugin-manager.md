# On-device Plugin Manager

Sampler workflows needed a way to browse community effects and install them without moving the SD card to desktop storage. The Sample Mods feed lists MPC effects alongside instruments and other packages for separate hosts. The manager keeps those categories visible and enables installation for compatible MPC SDK packages.

Settings opens the 320 × 240 Plugin Manager. SamplOS requests an IPv4 DHCP lease from the computer’s Internet Sharing service over the MPC USB network. HTTPS and DNS use the leased source address and a temporary source-specific route. The MPC keeps its existing USB address and default route. The release build links curl and OpenSSL and includes root certificates, so downloads run on the MPC with certificate and hostname checks.

The card stays mounted on the MPC. The installer validates paths, sizes, manifests, and Linux ARM64 ELF headers, then stages each bundle before publishing it under `VST2 Plugins`. Existing bundles are preserved. After installation, the service thread publishes new effect instances to KnobFX and mixer inserts. Native instrument discovery continues to run at startup.

The catalog comes from [Sample Mods](https://samplemods.com/) under [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/). Release contents are downloaded from their creators. The manager uses the catalog's published ZIP links or the assets on its referenced GitHub release.

## Verification

- Run `python3 -m unittest discover -s tests -v` for the Python suite. Build `make build/mpc-plugin-network-smoke` for DHCP packet checks. Pass `--online` to exercise the direct HTTPS catalog and release path on an internet-connected test machine.
- Build `make build/mpc-plugin-install-smoke` and pass absolute paths to one or more MPC Sample release ZIPs. The smoke verifies staged installation and duplicate handling. It passed with [ECHO-16](https://samplemods.com/knob-fx/echo-16-mpc/) and [Dust Shot](https://samplemods.com/knob-fx/dberg-beats-mpc-plugins/) on a temporary card directory.
- The SDK Stereo Delay host smoke verifies that a newly discovered effect resolves an existing insert assignment without restarting, and that repeated discovery leaves it loaded once.
- The statically linked HTTPS smoke passed against the live catalog and ECHO-16 download. The changed C++ units compiled to Linux ARM64 objects. See [stock MPC USB networking](usb-internet-stock-kernel.md) for the Linux ARM64 build and physical USB verification.
