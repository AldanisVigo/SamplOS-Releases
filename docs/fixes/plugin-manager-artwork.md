# Plugin Manager artwork and compatibility

The original detail screen showed a shortened description but omitted the screenshots and left intended effect placement implicit. Plugin details now show the maker, release, summary, and compatibility labels. A compatible MPC effect shows both **Knob FX** and **Mixer Insert**, which are the destinations exposed by SamplOS. Effect tags describe the sound or processing category separately.

Push the encoder from the overview to see the gallery and turn it to select a screenshot. **B3 About** opens the scrollable description with catalog metadata. **B2 Releases** opens the package picker, where **B3 Install** starts the download. The manager gets artwork from the Sample Mods listing and keeps a small, bounded in-memory thumbnail cache. Artwork is attributed to the maker and the [Sample Mods listing](https://samplemods.com/). Catalog data is under [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/).

## Verification

- `make build/mpc-plugin-artwork-smoke` checks catalog paths and rejects malformed data. With `--online`, it downloads and decodes the published ECHO-16 thumbnail and its alternate screenshot.
- The overview, gallery, and About screens were rendered with ECHO-16 artwork at 320 × 240, and the ARM64 app passed its DSP self-test.
- The previous stock-kernel fix was verified on the physical MPC. It fetched the catalog over USB, installed ECHO-16 into a disposable SD-card folder, and loaded it into both KnobFX and the mixer effect catalog.
