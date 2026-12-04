# OpenSampl dependency preparation

This ZIP **does not contain** JUCE or the Docker builder image. They must be downloaded once on an internet-connected Mac; do not claim this archive is self-contained.

Prerequisites: macOS with Git, Python 3, Docker Desktop installed and running, and internet access during preparation.

1. Run `./prepare-dependencies.sh` from the project directory while online. This fetches pinned JUCE 9.0.5 (revision `d60b7a78030661574a615b586d9325ba7a7fa7dd`), builds an ARM64 Debian builder with the required native development libraries, and exports it to `build/offline/opensampl-builder-arm64.tar`.
2. Run `./build-offline.sh` to compile and test without downloading dependencies.
3. To make a *fully self-contained source bundle* after step 1, archive the entire project including `build/deps/JUCE` and `build/offline/opensampl-builder-arm64.tar`. Keep third-party license files intact. The exported image may be large.

The scripts do not prove the application compiles. Actual compiler and runtime failures must still be addressed.
