# Bundled Stem Runtime

Beta .27 contained the Stems screen and a separate Python setup helper. The installer now places the worker, ONNX Runtime library, four models, and their notices inside `SamplOS/StemRuntime/`. Copying the supplied folders to the SD card is enough to use Stems and SmartKit. The helper stays out of the installer ZIP.

The private release packager requires a complete runtime for SamplOS ZIPs. Stage the official ARM64 ONNX Runtime 1.19.2 library and notices, compile and strip `tools/stem_worker.cpp` with `tools/build_stem_worker.sh`, and convert the Deezer Spleeter v1.4.0 four-stem checkpoint with `tools/export_upstream_stems.py`. Provide the staged directory to `make_release.py` or `release.sh` using `--app opensampl --stem-runtime DIR`. Keep the component notices and upstream checkpoint details in the runtime directory. The optional AI Full Install tool accepts this boot package and avoids duplicating the Stem Runtime entries.

The release tests check that the boot ZIP includes the complete runtime, omits the Python helper, and rejects a missing model. The stripped ARM64 worker processed a short stereo WAV through all four converted models. It wrote four valid stereo float WAVs with the expected duration, using the included library without an external library path.
