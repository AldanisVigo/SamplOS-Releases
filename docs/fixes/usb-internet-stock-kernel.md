# Plugin Manager on the stock MPC USB network

The MPC successfully obtained a DHCP lease from macOS Internet Sharing, but downloading the catalog initially stopped at route setup. The firmware ships BusyBox `ip` without its rule command, and its kernel reports `CONFIG_IP_ADVANCED_ROUTER` disabled. The kernel therefore rejected the source-policy rule even over rtnetlink.

SamplOS now configures its leased address through rtnetlink. On a kernel without source-policy routing, it adds temporary exact IPv4 routes to the sharing gateway, DHCP-provided DNS servers, and the resolved HTTPS endpoints. It removes those routes and the leased address when the operation finishes. The stock USB subnet and default routing remain available.

## Verification

- The Linux ARM64 build, DSP self-test, and live HTTPS smoke passed. An isolated Linux ARM64 test also exercised adding and removing native policy routes on a kernel that supports them.
- The test app staged in MPC RAM, passed the on-device self-test and SHA-256 check, and started on the MPC Sample firmware with kernel `6.18.59-imb-2026-10-26-rt9`.
- A native on-device probe fetched 250 Sample Mods listings through macOS Internet Sharing and resolved the ECHO-16 release. The physical Plugin Manager screen then displayed 207 Knob & Mixer FX results after scanning. The MPC's original USB route was the only IPv4 route after the probe exited. macOS moved the adapter into its sharing bridge, so the test deployment used the existing trusted SSH host key over the USB IPv6 link.
