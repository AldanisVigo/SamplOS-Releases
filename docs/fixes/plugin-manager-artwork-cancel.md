# Plugin Manager artwork switch race

## Symptom

Opening a plug-in without screenshot URLs while the previous plug-in's artwork was still downloading could leave a stale artwork task running, and the service thread indexed an empty `pluginManagerArtworkUrls` array when that task finished.

## Cause

`loadPluginArtwork()` returned early for an empty gallery without cancelling the in-flight fetch, and `servicePluginManager()` read `pluginManagerArtworkUrls[pluginManagerArtworkIndex]` unconditionally when any artwork future completed.

## Change

`loadPluginArtwork()` now clears the displayed image and cancels an active fetch when the selected plug-in has no artwork URLs. The service completion path bounds-checks the gallery index before reading the wanted URL.

## Verification

- `make build/mpc-plugin-network-smoke build/mpc-plugin-artwork-smoke build/mpc-plugin-install-smoke`
- `python3 -m unittest discover -s tests`
- The ARM64 release build and on-device verification remain follow-up items while the MPC is offline.
